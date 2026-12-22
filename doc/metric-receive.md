**Language / Язык:** [English](metric-receive.md) | [Русский](ru/metric-receive.md)

# Receiving metrics

Alligator can sit in front of Prometheus as the process that accepts pushes, answers scrapes, and runs on-demand blackbox checks. This page is the walkthrough. Field lists stay in [entrypoint](entrypoint.md), [cluster](cluster.md), and [probe](probe.md).

One process can listen on several ports. HTTP ports share authentication. UDP ports do not: StatsD and Graphite plaintext have no headers, so restrict them with `allow` / `deny` and keep Basic auth and the time-based secret on the HTTP port that Prometheus scrapes.

```
entrypoint {
    handler prometheus;
    tcp 1111;
    format prometheus;
    ttl 5m;
    allow 10.0.0.0/8;
}
```

`GET /` and `GET /metrics` return the series stored on that entrypoint. `ttl` drops StatsD, Graphite, Pushgateway, and OTLP series that have not been updated. `ttl 0` keeps them until restart.

## Blackbox

Two different jobs use the name blackbox.

**On demand.** Prometheus (or a script) calls `GET /probe`, the same shape as blackbox_exporter. Define a `probe` module first. There are no built-in module names. The handler starts the check and returns the last result immediately; the first call for a new target is often empty.

```
entrypoint {
    handler prometheus;
    tcp 9115;
}

probe {
    name http_2xx;
    prober http;
    valid_status_codes 2xx;
    timeout 5s;
}

probe {
    name icmp;
    prober icmp;
    timeout 5s;
    loop 10;
    percent 0.5;
}
```

```
curl -sG 'http://127.0.0.1:9115/probe' \
  --data-urlencode 'module=http_2xx' \
  --data-urlencode 'target=example.com'
```

`target` is a host or `host:port`. The scheme comes from `prober` and `tls`. Use `tls on` with `prober http` for HTTPS. `prober grpc` runs `grpc.health.v1.Health/Check`; TLS is `tls on` on the module, not a scheme on `target`. Scheduled checks of a fixed URL list belong in `aggregate { blackbox … }`, not on this port. Full copy-paste configs for both modes: [blackbox](blackbox.md). Fields: [probe](probe.md) and [blackbox parser](parsers/blackbox.md).

## StatsD

StatsD is accepted on the default `handler prometheus` entrypoint, over UDP or TCP. Dots in the name become underscores. `|g` and `|ms` replace the series (a gauge). `|c` adds to it. DogStatsD tags after `#` become labels.

```
entrypoint {
    handler prometheus;
    udp 127.0.0.1:8125;
    tcp 8125;
    ttl 5m;
    allow 10.0.0.0/8;
}
```

```
printf 'app.queue.depth:12|g|#host:web01\n' | nc -u 127.0.0.1 8125
printf 'app.requests:1|c|#host:web01,env:prod\n' | nc 127.0.0.1 8125
```

The stored series are `app_queue_depth{host="web01"}` and `app_requests{host="web01",env="prod"}`. `mapping` rewrites globbed names before they are stored. See [entrypoint — mapping](entrypoint.md#mapping).

## Graphite

Graphite plaintext is the same ingest path: `name value [timestamp]`. The timestamp is ignored. The value replaces the series, same as a gauge. Dots in the path become underscores.

```
entrypoint {
    handler prometheus;
    tcp 2003;
    udp 2003;
    ttl 5m;
    allow 10.0.0.0/8;
    mapping {
        template servers.*.cpu.*;
        name node_cpu;
        label host "$1";
        label mode "$2";
        match glob;
    }
}
```

```
printf 'servers.web01.cpu.user 12.5 %s\n' "$(date +%s)" | nc 127.0.0.1 2003
```

With that mapping the series is `node_cpu{host="web01",mode="user"}`. Without a mapping the name is `servers_web01_cpu_user`: `web02` is another name, not a `host` label. Two agents that send the same path still overwrite one gauge.

Pushgateway text on `POST /metrics/job/...` is the HTTP equivalent. It is covered in [entrypoint](entrypoint.md#pushgateway-body-formats). `metric_aggregation count` sums Pushgateway counters and histograms inside Alligator. StatsD and Graphite already choose add versus replace with `|c` and a bare value, so that option does not apply to them.

## OTLP

OTLP metrics are accepted on the same `handler prometheus` HTTP entrypoint at `POST /v1/metrics` — the usual OpenTelemetry HTTP metrics path (port `4318` in collector defaults; here any `tcp` / `tls` you configure). Point an OTLP HTTP exporter at that listen address; the path stays `/v1/metrics`. OTLP/gRPC exporters use a separate `handler otlp_grpc` listener; see [OTLP/gRPC](#otlpgrpc) below.

Body encodings:

- **JSON** — `ExportMetricsServiceRequest` with a `resourceMetrics` array (default when the body looks like JSON)
- **Protobuf** — same request in OTLP wire format when `Content-Type` is `application/x-protobuf`, `application/protobuf`, or `application/octet-stream`, or when the body is not JSON
- **gzip** — `Content-Encoding: gzip` is inflated before JSON or protobuf parse. Other encodings such as `br` or `deflate` return `415`. A truncated gzip body or an inflate bomb over the 16 MiB cap returns `400`.

Only **gauge** and **sum** number data points are stored. Histogram, exponential histogram, and summary metrics are ignored. A monotonic sum is tagged as a counter for exposition; non-monotonic sums and gauges are gauges. Each push **replaces** the series value (absolute OTLP values), it does not add like StatsD `|c`.

Resource attributes and data-point attributes become labels (merged; resource first). Attribute keys keep letters, digits, `_`, `:`, `.`, and `-`; other characters become `_`. Metric names go through the same Prom/StatsD validator and normalizer as other push paths.

```
entrypoint {
    handler prometheus;
    tcp 4318;
    ttl 5m;
    allow 10.0.0.0/8;
}
```

```
curl -sS -D- http://127.0.0.1:4318/v1/metrics \
  -H 'Content-Type: application/json' \
  -d '{
  "resourceMetrics": [{
    "resource": {
      "attributes": [
        {"key": "service.name", "value": {"stringValue": "demo"}}
      ]
    },
    "scopeMetrics": [{
      "metrics": [{
        "name": "demo_queue_depth",
        "gauge": {
          "dataPoints": [{
            "asDouble": 12,
            "attributes": [
              {"key": "host", "value": {"stringValue": "web01"}}
            ]
          }]
        }
      }]
    }]
  }]
}'
```

A successful ingest returns `202` with `{"linesOk":N,"linesInvalid":M}`. Non-`POST` is `405`. An unparseable body is `400`. Any invalid data points in an otherwise parsed payload also yield `400` with the counts in the body. Scraped series for the example above look like `demo_queue_depth{service.name="demo",host="web01"}`.

`metric_filter`, `add_label`, and `metricstransform` apply on this path the same way as on StatsD / Pushgateway. Auth on the entrypoint covers `/v1/metrics` like other HTTP pushes.

HTTP ingest still stores only gauge and sum number points. Histogram, exponential histogram, and summary metrics stay ignored. To **send** metrics out as OTLP, use an [action](action.md) with `serializer otlp`, `otlp_protobuf`, or `otlp_grpc`.

## OTLP logs

OTLP logs are accepted on the same `handler prometheus` HTTP entrypoint at `POST /v1/logs` (JSON or protobuf, same Content-Type rules as `/v1/metrics`, including `Content-Encoding: gzip`). Each `logRecord` becomes one flat JSON document on `log_channel_out`:

| OTLP | document field |
|------|----------------|
| `body` | `message` |
| `timeUnixNano` / `observedTimeUnixNano` | `@timestamp` (RFC3339) |
| `severityText` / `severityNumber` | `severity` / `severity_number` |
| resource + record `attributes` | flat keys (record wins on collision) |
| `traceId` / `spanId` | `trace_id` / `span_id` |

```
log_channel {
    name otlp-logs;
    dest "http://writer:secret@logs.example.com:9200/otlp-logs/_bulk";
    log_format elastic;
}

entrypoint {
    handler prometheus;
    tcp 4318;
    log_channel_out otlp-logs;
    # optional VRL remap (top-level vrl { name otlp_remap; script ... })
    # vrl otlp_remap;
}
```

Point an OTLP HTTP exporter at the listen address; the path stays `/v1/logs`. Without `log_channel_out`, records are counted but not shipped (warn once per request).

Optional `vrl <name>` on the entrypoint runs that compiled VRL program with the flat document as the event. Emit via `.log` / `.logs`, or leave them unset to ship the whole remapped event object. If `vrl` is set but the program is missing, the record is dropped (`linesInvalid`). On this sync path `http_request` / `dns_lookup` / `reverse_dns` are disabled (error, no egress).

Hard caps per request: 10000 `logRecords`, 128 attributes per record. Mapped fields (`message`, `@timestamp`, `severity`, `severity_number`, `trace_id`, `span_id`) cannot be overwritten by attributes. Prefer entrypoint `auth` and `limit` on exposed ports.

Response shape matches metrics: `202` + `{"linesOk":N,"linesInvalid":M}`; any invalid record → `400` with the same counters. Counters: `alligator_otlp_logs_records_total{result}`, `alligator_otlp_logs_requests_total{status}`.

gRPC log export uses `handler otlp_grpc` on a dedicated port; see [OTLP/gRPC](#otlpgrpc).

## OTLP traces

OTLP traces are accepted on the same `handler prometheus` HTTP entrypoint at `POST /v1/traces` (JSON or protobuf, same Content-Type rules as `/v1/metrics`, including `Content-Encoding: gzip`). gRPC trace export uses `handler otlp_grpc`; see [OTLP/gRPC](#otlpgrpc).

Each span is processed independently. Log lines keep `trace_id`, so a log store can group them; a waterfall is drawn by Jaeger or Tempo after `forward`. Tail sampling and a service graph stay with those backends:

- **Forward.** If `otlp_traces { forward <url>; forward_enable on; }` is set, the ingest payload and `Content-Type` are queued to that Jaeger / OTLP HTTP URL (async HTTP oneshots). Gzip bodies are inflated first, then forwarded as the original `Content-Type` (JSON or protobuf). The ingest handler does not wait for the backend. Local metric/log filters do not change the forwarded payload. Up to **64** forwards may be in flight at once; additional payloads are dropped (`alligator_otlp_traces_forward_total{result="drop"}`). Each forward uses its own aggregator key (monotonic id), so concurrent posts to the same URL are not collapsed. URL `user:pass@host` is sent as HTTP Basic auth to the backend (not logged). Forward TLS uses default client verification for the Jaeger host; entrypoint **server** TLS cert/key/CA are not reused as outbound client material. Set `forward_enable off` to keep the URL in config but stop forwarding after reload (`/conf` round-trip includes `forward_enable`).
- **Metrics.** RED counters plus a duration histogram, with a tight label allowlist. Default labels: `service.name`, `span.name`, `span.kind`, `status.code`. `trace_id`, `span_id`, `db.statement`, `url.full`, and user ids are never metric labels. Default kinds: `server`, `client`, `consumer`, `producer`. `internal` is excluded unless you list it in `include_kind`.
- **Logs.** One JSON document per span and per span event on `log_channel_out`, default **errors only**. Every line carries `trace_id`. Optional entrypoint `vrl` remaps the document the same way as `/v1/logs`. Default excluded attributes: `db.statement`, `http.request.header.authorization`.

```
otlp_traces {
    name default;
    forward http://jaeger.example:4318/v1/traces;
    metrics {
        enable on;
        include_kind server client consumer producer;
        exclude_kind internal;
        include_service checkout payments;
        min_duration 0;
        label service.name;
        label span.name;
        label span.kind;
        label status.code;
        label http.route;
        label http.request.method;
        label http.response.status_code;
        label db.system;
        histogram traces_span_duration_seconds;
        counter traces_span_calls_total;
        counter traces_span_errors_total;
    }
    logs {
        enable on;
        emit span;
        emit event;
        when error;
        slow 500ms;
        include_service checkout payments;
        exclude_attr db.statement;
        exclude_attr http.request.header.authorization;
    }
}

log_channel {
    name traces-logs;
    dest "http://writer:secret@logs.example.com:9200/traces-logs/_bulk";
    log_format elastic;
}

entrypoint {
    handler prometheus;
    tcp 4318;
    otlp_traces default;
    log_channel_out traces-logs;
    # optional VRL remap
    # vrl traces_logs;
}
```

If the entrypoint omits `otlp_traces`, Alligator still accepts `/v1/traces` with the built-in defaults (metrics on, error logs, no forward). If the entrypoint names an `otlp_traces` block that does not exist, a **WARN** is logged and the same built-in defaults apply. With `logs { enable on; }` but no `log_channel_out` (and no entrypoint `vrl`), span logs are counted but not shipped — same WARN as OTLP logs. `exclude_*` wins over `include_*`. Empty `include_service` means all services. An empty metrics `label` list falls back to the safe default set. Custom counter/histogram names are normalized like other OTLP metric names (`_bucket` / `_sum` / `_count` suffixes included).

Label keys keep OTLP dots (`service.name`), matching `/v1/metrics` ingest. Histogram buckets are the usual Prometheus seconds: `0.005 0.01 0.025 0.05 0.1 0.25 0.5 1 2.5 5 10`.

Example after a 120ms error server span `POST /checkout`:

- `traces_span_calls_total{service.name="checkout",span.name="POST /checkout",span.kind="server",status.code="ERROR"}`
- `traces_span_errors_total{...}`
- `traces_span_duration_seconds_bucket` / `_sum` / `_count`

Log documents follow OTLP logs flattening: `@timestamp` RFC3339, `message`, `severity`, resource attributes as flat keys, plus `trace_id`, `span_id`, `parent_span_id`, `span_name`, `span_kind`, `duration_ms`, `status_code`, `status_message`.

```
curl -sS -D- http://127.0.0.1:4318/v1/traces \
  -H 'Content-Type: application/json' \
  -d '{
  "resourceSpans": [{
    "resource": { "attributes": [
      {"key": "service.name", "value": {"stringValue": "checkout"}}
    ]},
    "scopeSpans": [{ "spans": [{
      "traceId": "4bf92f3577b34da6a3ce929d0e0e4736",
      "spanId": "00f067aa0ba902b7",
      "name": "POST /checkout",
      "kind": 2,
      "startTimeUnixNano": "1700000000000000000",
      "endTimeUnixNano": "1700000000120000000",
      "status": { "code": 2, "message": "checkout failed" }
    }]}]
  }]
}'
```

Hard caps per request: 10000 spans, 128 attributes per span, 128 events per span. Response shape matches metrics/logs: `202` + `{"linesOk":N,"linesInvalid":M}`; any invalid span → `400`. JSON must include a `resourceSpans` array (empty array is OK); other JSON objects → `400`. Truncated or invalid protobuf after a trace payload has started → `400` (some spans may already have been written to metrics/logs). Counters: `alligator_otlp_traces_spans_total{result}`, `alligator_otlp_traces_requests_total{status}`, `alligator_otlp_traces_forward_total{result}` (`ok` / `fail` / `drop`).

`GET /v1/traces` (and `GET /v1/metrics`, `GET /v1/logs`) returns **405** — do not use the OTLP paths for scrapes.

HTTP entrypoint `authorize` / body size limits apply like other push routes on the same listener. `Content-Encoding: gzip` is accepted; `br` and `deflate` still return `415`.

## OTLP/gRPC

Default OpenTelemetry gRPC exporters speak HTTP/2, not the HTTP `/v1/*` paths. Put them on a dedicated entrypoint. Those exporters often target port `4317`; Alligator listens on whatever `tcp` or `tls` you set.

```
entrypoint {
    handler otlp_grpc;
    tcp 4317;
    ttl 5m;
    allow 10.0.0.0/8;
    log_channel_out otlp-logs;
    otlp_traces default;
    # grpc_max_recv 4m;
    # grpc_max_inflate 16m;
}
```

Cleartext clients use HTTP/2 prior knowledge (`PRI * HTTP/2.0`). There is no h2c Upgrade, and this listener does not serve `/metrics`, `/api/v1`, or HTTP `/v1/metrics|logs|traces`. Keep scrape and HTTP ingest on `handler prometheus`.

On `tls`, the listener selects ALPN `h2` and closes clients that do not negotiate it.

Unary Export only:

- `/opentelemetry.proto.collector.metrics.v1.MetricsService/Export`
- `/opentelemetry.proto.collector.logs.v1.LogsService/Export`
- `/opentelemetry.proto.collector.trace.v1.TraceService/Export`

A successful call returns HTTP/2 `:status 200`, `content-type: application/grpc`, an uncompressed Export response, and trailer `grpc-status: 0`. Failures still use HTTP/2 `200` with a gRPC trailer: `12` unknown method, `3` bad content-type / gzip / protobuf, `9` rejected `limit { }` config, `16` missing auth, `7` rejected auth or authorize, `8` rate limit or payload over cap, `14` no parser context. `allow` ACL denial closes the TCP connection before any HTTP/2 or gRPC response (no `grpc-status` trailer).

gzip is accepted when the gRPC compress flag is `1` and `grpc-encoding` is `gzip`. The server advertises `grpc-accept-encoding: gzip`. Responses stay uncompressed. Default caps are 4 MiB compressed (`grpc_max_recv`) and 16 MiB inflated (`grpc_max_inflate`). At most 32 concurrent streams are accepted on one connection.

`allow`, `auth`, `authorize`, `limit`, `log_channel_out`, and `otlp_traces` reuse the same entrypoint policy as HTTP ingest. Auth is read from gRPC metadata (`authorization`, the configured authorize header/cookie, and `bind header` values), not from an HTTP/1 `401` body. Rate-limit rules may use either the Export method path above or the matching HTTP path (`/v1/metrics`, `/v1/logs`, `/v1/traces`); an explicit Export-path rule still matches that RPC only. A rejected `limit { }` block does not leave gRPC unlimited — Export fails with `grpc-status: 9`. Trace processing matches HTTP `/v1/traces`: RED metrics, optional error logs, and optional HTTP protobuf forward after inflate.

Counters include `alligator_otlp_grpc_requests_total{signal,status}`, `alligator_otlp_grpc_connections_total`, `alligator_otlp_grpc_streams_total`, `alligator_otlp_grpc_gzip_total{result}`, `alligator_otlp_grpc_auth_failures_total`, and `alligator_otlp_grpc_drops_total`.

Remaining limits versus a full Collector: unary Export only (no streaming RPC, no Jaeger Query), gzip only (`deflate` / `snappy` / `zstd` return `12`), and HTTP/1 plus HTTP/2 are not multiplexed on one port.

Point the exporter at the same listen address as the entrypoint. For the example above:

```
OTEL_EXPORTER_OTLP_PROTOCOL=grpc
OTEL_EXPORTER_OTLP_ENDPOINT=http://127.0.0.1:4317
OTEL_EXPORTER_OTLP_COMPRESSION=gzip
```

## Cluster, gauges, and several hosts

Counters and histograms do not need a cluster: aggregate them in PromQL (`sum`, `rate`, `histogram_quantile`). Gauges do.

When high availability is not required, run one Alligator per server and scrape that host. The gauge stays where it was pushed.

To spread writers across several Alligators without oplog, pin each client to one node with sticky sessions in nginx (`ip_hash` or a sticky cookie).

`DELETE /metrics/job/...` removes series only on the node that receives the request. That holds for a per-host installation and for sticky sessions on the balancer. If the request can land on any node, expire the series with `ttl` instead of DELETE.

`cluster { type oplog }` copies received samples to other Alligator nodes. `sharedlock` is the other type: it makes an `aggregate` crawl run on one node, and it does not replicate pushes.

Each receiver lists the same servers and sets `instance` to its own `host:port` from that list. The string must match.

```
cluster {
    name recv;
    type oplog;
    size 10000;
    sharding_key __name__;
    replica_factor 2;
    servers recv1.example:1111 recv2.example:1111;
}

entrypoint {
    handler prometheus;
    tcp 1111;
    udp 8125;
    cluster recv;
    instance recv1.example:1111;
    ttl 5m;
}
```

`recv2` is the same block with `instance recv2.example:1111`.

`sharding_key __name__` (the default) places every sample of a metric name on one primary. `replica_factor 2` keeps that primary copy and one more node. A gauge is replaced, not added: the latest value for a series wins on the primary, and the replica stores that same value. A StatsD `|c` still increments on the primary. The copy forwarded to another node follows the datatype. Counter and histogram copies are added. Gauge and untyped copies are replaced. StatsD and Graphite samples are untyped unless you opt into `metric_aggregation`, so their replicas replace.

That is why a host label matters. Two agents pushing `queue_depth` with no label are one series, and the later gauge overwrites the earlier one on whichever node owns that name. Push `queue_depth` with `host=web01` and `host=web02` and both series stay. To pin a series by host instead of by name, set `sharding_key host` (the label value is the hash input; a missing label does not add a key).

The primary stores the series in the entrypoint namespace. A replica copy is stored under `<cluster>:<primary-instance>`, for example `recv:recv1.example:1111`. Scrape it with `GET /metrics?namespace=recv:recv1.example:1111`. `GET /oplog` shows the replication log. See [cluster](cluster.md).

## Who may push and scrape

HTTP authentication is per entrypoint. It covers scrape, Pushgateway, OTLP `/v1/metrics`, `/probe`, and the API. It does not cover UDP.

Static methods are `auth basic`, `auth bearer`, and `auth other`. Any one of them is enough. Missing credentials are 401. Present but wrong credentials are 403.

The time-based secret is a second group. `GET /authorize` returns the current code and does not itself require a previous code. `period` is the bucket size. Clients may present the current bucket or one bucket on either side. `validate cookie` reads the cookie. `validate header` reads `header_name` (default `X-Alligator-Auth`), which is not the `Authorization` header. `bind remote_addr`, `bind header <name>`, and `bind cookie <name>` tie that code to the accepted address, a request header, and a cookie. The same values must be on the mint request and on later requests. See [authorize](entrypoint.md#authorize).

`satisfy` combines the two groups:

| Config | Accept the request when |
|--------|-------------------------|
| `satisfy any` (default) | Basic/bearer/other succeeds, or the time-based code is valid |
| `satisfy all` | Both succeed |

`GET /authorize` always skips only the time-based check. With `satisfy all` and `auth basic`, minting still needs the password.

Basic **or** cookie:

```
entrypoint {
    handler prometheus;
    tcp 1111;
    auth basic metrics:change-me;
    satisfy any;
    authorize {
        secret change-me-too;
        period 30s;
        set cookie;
        validate cookie;
        cookie_name alligator_auth;
    }
}
```

```
curl -sD- -u metrics:change-me http://127.0.0.1:1111/authorize
curl -s -u metrics:change-me http://127.0.0.1:1111/metrics
curl -s --cookie alligator_auth=<hex> http://127.0.0.1:1111/metrics
```

Header instead of a cookie: `set header`, `validate header`, then send `X-Alligator-Auth: <hex>` on the scrape or push. `set json` returns `{"secret","period","expires"}` for a client that does not want `Set-Cookie`. JSON `expires` is the end of the current bucket. The code stays valid through the next bucket as well.

Basic **and** header:

```
entrypoint {
    tcp 1111;
    auth basic metrics:change-me;
    satisfy all;
    authorize {
        secret change-me-too;
        period 30s;
        set json;
        validate header;
        header_name X-Alligator-Auth;
    }
}
```

```
code=$(curl -s -u metrics:change-me http://127.0.0.1:1111/authorize | sed -n 's/.*"secret":"\([0-9a-f]*\)".*/\1/p')
curl -s -u metrics:change-me -H "X-Alligator-Auth: $code" http://127.0.0.1:1111/metrics
```

`allow` / `deny` still run at accept time, before this HTTP check. See [entrypoint — auth](entrypoint.md#auth) and [authorize](entrypoint.md#authorize).

## What to keep

`metric_filter` drops samples at ingest, before `add_label` and `metricstransform`. A label added with `add_label` cannot be used in the filter. Excludes win. If any `include` rule exists, the name must match one of them.

```
entrypoint {
    handler prometheus;
    tcp 1111;
    udp 8125;
    metric_filter {
        include ^app_ match_type regexp;
        include ^node_cpu match_type regexp;
        include ^probe_ match_type regexp;
        exclude_label env test match_type strict;
    }
}
```

An include-only filter also drops `alligator_*` series ingested on that same context, including session metrics. Add an include for the names you still want, or use excludes only. The first `metric_filter` block on the entrypoint wins. Later blocks are ignored. See [entrypoint — metric_filter](entrypoint.md#metric_filter).
