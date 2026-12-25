**Language / Язык:** [English](prometheus_metrics.md) | [Русский](../ru/parsers/prometheus_metrics.md)

## OpenMetrics / Prometheus metrics

Scrapes any HTTP(S), file, `exec://` command, or other transport that returns Prometheus text or OpenMetrics exposition format.

### Connection URL

Any aggregator transport with body content, typically:

```
http://host/metrics
https://host/metrics
file:///path/to/metrics.txt
exec:///usr/local/libexec/app-metrics.sh
kafka://127.0.0.1:9092/prom-text?group.id=alligator-prom
```

Kafka topic consume (OpenMetrics text on the topic): see [kafka_logs.md](kafka_logs.md).
### Example

```
aggregate {
    prometheus_metrics http://localhost/metrics;
}
```

HashiCorp Vault (no dedicated handler — same Prometheus parser, token via `env=`):

```
aggregate {
    prometheus_metrics http://127.0.0.1:8200/v1/sys/metrics?format=prometheus
        env=X-Vault-Token:${VAULT_TOKEN};
}
```

See [vault.md](vault.md) for TLS and Vault telemetry notes.

OpenClaw Gateway (native Prometheus, bearer via `env=`; prefer this over a public `/metrics`):

```
aggregate {
    prometheus_metrics http://127.0.0.1:18789/api/diagnostics/prometheus
        'env=Authorization:Bearer ${OPENCLAW_GATEWAY_TOKEN}';
}
```

Re-export from Alligator so scrapers never hold the Gateway operator token. `entrypoint` `auth` is optional (omit `auth bearer` for an open scrape port, or add it / TLS / `allow`/`deny` if you want Alligator protected). Filesystem session/cron/workspace metrics use the dedicated [`openclaw`](openclaw.md) handler.

Kafka broker JMX via [jmx_exporter](https://github.com/prometheus/jmx_exporter) sidecar (JVM/request metrics; partition offsets and consumer lag come from the `kafka` parser instead — [kafka.md](kafka.md)):

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    prometheus_metrics http://127.0.0.1:5556/metrics;
}
```

From a file (optional state / notify for filetailer):

```
aggregate {
    prometheus_metrics file:///var/run/keepalived_time_state state=save notify=true;
}
```

### Scripts that print metrics (`exec://`)

Use this when a local script already prints Prometheus text or OpenMetrics on stdout. `prometheus_metrics` runs the command, reads stdout, and stores the series as written.

The collector command is the text after `exec://`. Quote the URL when the command contains spaces. The command is limited to 231 bytes; put a longer command in a script file and point the URL at that file.

```
aggregate {
    prometheus_metrics 'exec:///usr/local/libexec/app-metrics.sh' timeout=5s period=15s;
}
```

Example script:

```
#!/bin/sh
printf '%s\n' '# HELP app_queue_depth Jobs waiting in the local queue.'
printf '%s\n' '# TYPE app_queue_depth gauge'
printf 'app_queue_depth %s\n' "$(cat /var/run/app/queue.depth)"
```

Prefer an absolute path. The Alligator service often has a short `PATH`, and the script runs as the Alligator user. That user must be able to execute the script and read the files it opens.

Pass environment variables with `env=NAME:value`. The first colon separates the name from the value:

```
aggregate {
    prometheus_metrics 'exec:///usr/local/libexec/app-metrics.sh' env=APP_QUEUE:main;
}
```

Alligator starts the global `process_shell` (default `/bin/sh`) as `process_shell -s` and feeds the command on the shell stdin. stderr is discarded, so metrics belong on stdout.

A non-zero exit still parses the stdout collected for that run. Each run also exports `alligator_process_exit_status` and `alligator_process_term_signal`, labeled with the command, `proto="shell"`, `type="aggregator"`, and `parser="prometheus_metrics"`.

`timeout` defaults to 5s. When the timeout fires, Alligator parses the stdout collected so far and sends `SIGTERM`. Raise `timeout` when the script needs longer.

Without `period`, the command repeats on `aggregate_period` (default 10s). `period` sets a separate interval for that target.

Local configuration may use `exec://`. Remote sources (HTTP API, etcd, Consul, Kubernetes annotations) accept `exec` only when the local configuration file adds `exec` to [`url_scheme_allow`](../configuration.md#url_scheme_allow). The collector command is the `exec://` URL; see [`script`](../aggregate.md#script) on the aggregate page.

### Metrics

Metric names and labels are taken from the exposition text as written by the exporter (passthrough into the Alligator metric store).
