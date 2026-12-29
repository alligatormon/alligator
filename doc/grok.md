# Grok
This context allows you to parse logs into metrics like Elasticsearch’s Grok parser.


## key
Default: -\
Plural: no

Specifies the name of the context. It can be used as a reference in the scheduler or in the API.


## name
Default: -\
Plural: no

The name of the metric.


## match
Default: -\
Plural: no

A template used to match a log string. The captured fields are extracted and added as labels.

Matching uses a regular expression engine (the same as amtail / selectors). `%{PATTERN:field}`
becomes a named group `(?<field>...)`. Capture names must be `[A-Za-z_][A-Za-z0-9_]*`.
Alligator sanitizes Elastic-style names (`[process][name]`, `field:int`) to
`process_name` / `field` before compile. Prefer writing those names in
templates (`client_ip`, not `client-ip`).


## log\_channel\_out (transformed logs)
When the aggregate/entrypoint sets `log_channel_out` and a line **matches**, Alligator
emits one **flat** JSON document to that channel: named captures plus `message`
(the matched line). Metrics are still produced as usual (dual sink), except
`type none`, which ships the document and emits no series.
This is an Alligator extension — not part of Elastic Grok itself.

Requires `handler grok` on the entrypoint (not `handler log`). For a full UDP syslog →
OpenSearch rewrite example see
[configuration.md — Transformed log sink](configuration.md#transformed-log-sink-log_channel_out).


## bucket
Default: -\
Plural: yes

Enables the separation of input metrics into multiple buckets.


## quantiles
Default: -\
Plural: yes

Enables the calculation of quantiles using the metric values.


## counter
Default: -\
Plural: yes

Adds additional metric counters for each log line. Values are **accumulated**.

Format:
```
counter <metric name> <capture field>;
```


## gauge
Default: -\
Plural: yes

Adds additional **last-value** gauges for each log line. Values **replace** the
previous sample (`metric_add`), like grok_exporter `type: gauge`.

Format:
```
gauge <metric name> <capture field>;
```


## type
Default: counter (implicit)\
Plural: no

Sets the primary metric (`name` / optional `value`) behaviour:

- `type counter;` (default) — accumulate on each match  
- `type gauge;` — last-value set on each match (use with `value <field>;`)
- `type constant;` — last-value set to a fixed number from config on each match
  (use with `value <number>;`, default `1`). Captures become labels only; the
  sample value is not taken from the log. Useful when labels matter more than
  the numeric value (info-style series).
- `type none;` — do not emit the primary series or any `counter` / `gauge` /
  `bucket` / `quantiles` / `splited_*` on this pattern. Named captures are
  still written to `log_channel_out` when that channel is set. `name` stays
  required: it identifies the pattern, not a metric. `value` is ignored.
  Extra metric directives on the same block are ignored (logged once at load).
  Without `log_channel_out`, a match produces nothing (logged once).

```
grok {
  key pool;
  name pool_size;
  type gauge;
  value size;
  match '%{NUMBER:size}';
}
```

```
grok {
  key customword;
  name customword;
  type constant;
  value 1;
  match '%{WORD:word}';
}
```

```
grok {
  key app_syslog;
  name app_syslog;
  type none;
  match '^<%{NONNEGINT:syslog_pri}>%{GREEDYDATA:body}$';
}
```

Use a capture name other than `message` (e.g. `body` or `msg`) if you still
want the emit path to add the full matched line as `message` when that field is
absent. A capture named `message` becomes the document field and replaces the
raw line.


## value
Default: (counter/gauge: unset → primary sample defaults to `1`; constant: `1`)\
Plural: no

Meaning depends on `type`:

- `counter` / `gauge` — name of the capture field used as the metric sample
- `constant` — numeric literal written as the metric sample (string or number in JSON)
- `none` — ignored


## splited_tags
Default: -\
Plural: no

Specifies the splited labels (actual for nginx array-variables like $upstream_addr, $upstream_response_time and i.e)

Format:
```
splited_tags <separator> [label1] [label2] ... [labelN];
```


## splited_inherit_tag
Default: -\
Plural: no

Specifies the inherited labels from common level tags.

Format:
```
splited_inherit_tag [label1] [label2] ... [labelN];
```


## splited_counter
Default: -\
Plural: yes

Adds additional metric counters for each log line. It specially works for array-variables with separator specified by third argument.

Format:
```
splited_counter <metric name> <label name> <separator>
```


## splited_quantiles
Default: -\
Plural: yes

Enables the calculation of quantiles using the metric values. It specially works for array-variables with separator specified by third argument.

Format:
```
splited_quantiles <metric name> <label name> <separator> [quantile1] [quantile2] ... [quantileN];
```


## splited_bucket
Default: -\
Plural: yes

Enables the separation of input metrics into multiple buckets. It specially works for array-variables with separator specified by third argument.

Format:
```
splited_bucket <metric name> <label name> <separator> [bucket1] [bucket2] ... [bucketN];
```



This context should be used together with the global grok\_patterns option:
```
grok_patterns /etc/grok-patterns/patterns.conf;
```

This option accepts an array of file paths containing predefined data-type templates.
The file /etc/grok-patterns/patterns.conf provides a set of default patterns.
Users can override these defaults or add their own patterns by specifying additional files as the second and subsequent arguments.


## Overview
The examples of usage will be provided in the documentation, which will appear soon.

```
aggregate {
    grok file:///var/log/dmesg name=dmesg state=stream;
    grok kafka://127.0.0.1:9092/app-logs?group.id=alligator-grok name=dmesg;
}
grok_patterns /etc/grok-patterns/patterns.conf;
grok {
  key dmesg;
  name dmesg_event;
  match '%{TIMESTAMP}] %{WORD:process}';
}
```

Kafka topic consume: [kafka_logs.md](parsers/kafka_logs.md).

Kernel ring: `grok kmsg:// name=kernel_grok;` — same decoded lines as mtail and vrl. See [kmsg.md](kmsg.md).

Alternatively, you can use this as a local UDP endpoint that parses logs into metrics:
```
entrypoint {
        udp 1112;
        handler grok;
        grok customword;
}

grok_patterns /etc/grok-patterns/patterns.conf;

grok {
  key customword;
  name customword;
  match '%{WORD:word}';
}
```

You can test it as follows:
```bash
$ echo something | nc -u 0.0.0.0 1112
^C
$ curl -s localhost:1111 | grep custom
customword {word="something"} 1.000000
$
```

## Example with nginx:
```
aggregate {
    grok file:///var/log/nginx-access.log name=nginx log_level=off;
}

grok {
  key nginx;
  name nginx_log;
  match '%{IPORHOST:client_ip} - %{DATA} \[%{HTTPDATE}\] "%{DATA:request}" %{NUMBER:status} %{NUMBER:bytes} "%{DATA}" "%{DATA}" utadr="%{DATA:upstream_addr}" rt=%{DATA:response_time} ut="%{DATA:upstream_time}" us="%{WORD:upstream_status}';
  counter nginx_log_response_bytes bytes;
  quantiles nginx_log_response_time response_time 0.999 0.95 0.9;

  splited_tags ", " upstream_status upstream_addr;
  splited_inherit_tag server_name;
  splited_quantiles nginx_upstream_response_time upstream_time ", " 0.5 0.75 0.9;
}
```
