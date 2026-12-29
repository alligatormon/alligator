**Language / Язык:** [English](kafka.md) | [Русский](../ru/parsers/kafka.md)

# Kafka

The `kafka` parser talks to Kafka **brokers** over the native protocol using **librdkafka** (the same approach as [kafka_exporter](https://github.com/danielqsj/kafka_exporter): metadata, partition offsets, ISR/replicas, consumer-group lag).

Kafka publishes JVM, request, network, log, and replica-manager metrics over **JMX**. Collect those with the native [`jmx`](jmx.md) parser. [Prometheus jmx_exporter](https://github.com/prometheus/jmx_exporter) remains available when an existing sidecar or Java agent already serves that exposition.

To **consume application log lines** (or OpenMetrics text) from a topic and parse them with grok / mtail / vrl / `prometheus_metrics`, use a topic URL on those handlers — see [kafka_logs.md](kafka_logs.md).

| Source | What you get |
|--------|----------------|
| `kafka` (this parser, librdkafka) | Cluster brokers, topic partitions, high/low offsets, leader/replicas/ISR, under-replicated flag, consumer-group members/offsets/lag |
| `jmx` | Live broker and JVM MBean attributes: heap, GC, `BytesInPerSec`, `MessagesInPerSec`, request latencies, log flush, replica fetchers, controller state |
| `jmx_exporter` + `prometheus_metrics` | The same JMX surface, with the names emitted by that exporter or its Kafka rule file |

Keep the librdkafka parser for offsets and consumer-group lag. Add `jmx` on the broker JMX port for internals.

## Configuration

```
aggregate {
    kafka kafka://127.0.0.1:9092;
}
```

Default port is `9092`. Extra bootstrap brokers and librdkafka client options go in the URL query string (same `name=value` keys as librdkafka):

```
aggregate {
    kafka kafka://127.0.0.1:9092?bootstrap.servers=127.0.0.1:9092,127.0.0.2:9092;
    kafka kafka://127.0.0.1:9093?security.protocol=SSL&ssl.certificate.location=/etc/kafka/certs/kafka-client.crt&ssl.key.location=/etc/kafka/certs/kafka-client.key&ssl.ca.location=/etc/kafka/certs/kafka-ca.crt&enable.ssl.certificate.verification=false;
    kafka kafka://user:secret@127.0.0.1:9092?security.protocol=SASL_SSL&sasl.mechanism=SCRAM-SHA-256&ssl.ca.location=/etc/kafka/ca.pem;
}
```

TLS (`security.protocol=SSL` / `SASL_SSL` and `ssl.*`) needs a build where Conan `librdkafka` is built with `ssl=True` (OpenSSL). Without that, librdkafka rejects those options with `OpenSSL not available at build time`.

Username/password in the URL set `sasl.username` / `sasl.password` and default to `SASL_PLAINTEXT` + `PLAIN` unless query options override them.

Alligator-only query keys (not passed to librdkafka), same meaning as kafka_exporter:

| Key | Default | Meaning |
|-----|---------|---------|
| `topic_filter` | `.*` | Regex: topics to include |
| `topic_exclude` | `^$` | Regex: topics to skip |
| `group_filter` | `.*` | Regex: consumer groups to include |
| `group_exclude` | `^$` | Regex: consumer groups to skip |

```
aggregate {
    kafka kafka://127.0.0.1:9092?topic_filter=^app&topic_exclude=^__&group_filter=^cg-;
}
```

It is also useful to check the broker process, unit, and listeners:

```
system {
    process /kafka/;
    services kafka.service;
}

query {
    expr 'count by (src_port, process) (socket_stat{process="java", src_port="9092"})';
    make socket_match;
    datasource internal;
}

query {
    expr 'count by (src_port, process) (socket_stat{process="java", src_port="9999"})';
    make socket_match_jmx;
    datasource internal;
}
```

## Exported metrics

Metric names and labels match kafka_exporter.

| Metric | Labels | Description |
|--------|--------|-------------|
| `kafka_brokers` | — | Brokers in the cluster |
| `kafka_broker_info` | `id`, `address` | Broker identity (`value=1`) |
| `kafka_topic_partitions` | `topic` | Partition count |
| `kafka_topic_partition_current_offset` | `topic`, `partition` | High watermark |
| `kafka_topic_partition_oldest_offset` | `topic`, `partition` | Low watermark |
| `kafka_topic_partition_leader` | `topic`, `partition` | Leader broker id |
| `kafka_topic_partition_replicas` | `topic`, `partition` | Replica count |
| `kafka_topic_partition_in_sync_replica` | `topic`, `partition` | ISR count |
| `kafka_topic_partition_leader_is_preferred` | `topic`, `partition` | `1` if leader is replicas[0] |
| `kafka_topic_partition_under_replicated_partition` | `topic`, `partition` | `1` if ISR < replicas |
| `kafka_consumergroup_members` | `consumergroup` | Members in the group |
| `kafka_consumergroup_current_offset` | `consumergroup`, `topic`, `partition` | Committed offset |
| `kafka_consumergroup_current_offset_sum` | `consumergroup`, `topic` | Sum of committed offsets |
| `kafka_consumergroup_lag` | `consumergroup`, `topic`, `partition` | `high watermark − committed` (`-1` if unknown) |
| `kafka_consumergroup_lag_sum` | `consumergroup`, `topic` | Sum of lag |

Consumer-group series appear only when groups exist and the client can list committed offsets.

## Broker JMX

Alligator reads the broker over JRMP. No JVM is started inside Alligator. Credentials, TLS, ObjectName filters, and naming are the `jmx` target keys documented in [jmx.md](jmx.md).

### 1. Enable JMX on the broker

Remote JMX is off until `JMX_PORT` is set. Kafka then adds `com.sun.management.jmxremote.port` and, when that property is absent, `com.sun.management.jmxremote.rmi.port` with the same value, so the registry and the connector stay on one port.

```
export JMX_PORT=9999
export KAFKA_JMX_OPTS="-Dcom.sun.management.jmxremote=true \
  -Dcom.sun.management.jmxremote.authenticate=false \
  -Dcom.sun.management.jmxremote.ssl=false \
  -Dcom.sun.management.jmxremote.port=9999 \
  -Dcom.sun.management.jmxremote.rmi.port=9999 \
  -Djava.rmi.server.hostname=127.0.0.1 \
  -Djava.net.preferIPv4Stack=true"
```

`java.rmi.server.hostname` is the address written into the RMI stub. Set it to an address Alligator can reach. Bind JMX to localhost when Alligator runs on the broker host.

Kafka leaves JMX authentication and TLS off unless `KAFKA_JMX_OPTS` overrides them. Keep the port on loopback, or enable password authentication and TLS. Apache Kafka documents remote JMX security in [Monitoring](https://kafka.apache.org/documentation/#monitoring).

### 2. Scrape with `jmx`

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    jmx jmx://127.0.0.1:9999/jmxrmi;
}
```

The registry name is `jmxrmi`. The same target accepts the standard service URL:

```
jmx service:jmx:rmi:///jndi/rmi://127.0.0.1:9999/jmxrmi;
```

With no naming keys, every readable numeric attribute is `jmx_value`. ObjectName properties become labels:

```
jmx_value{object="kafka.server:type=ReplicaManager,name=UnderReplicatedPartitions",attribute="Value",domain="kafka.server",type="ReplicaManager",name="UnderReplicatedPartitions"} 0
```

Yammer meters such as `MessagesInPerSec` expose `Count`, `MeanRate`, `OneMinuteRate`, `FiveMinuteRate`, and `FifteenMinuteRate`. String attributes such as `RateUnit` are skipped. For `RequestHandlerAvgIdlePercent`, the idle ratio is `OneMinuteRate` (or `MeanRate`). `Count` on that meter is the number of updates.

To emit Prometheus JMX Exporter default names, set `jmx_exporter_names=on`. `jmx_lowercase_output_name=on` lowercases those names, the same way the exporter YAML key `lowercaseOutputName` does:

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    jmx jmx://127.0.0.1:9999/jmxrmi jmx_exporter_names=on jmx_lowercase_output_name=on;
}
```

That mode follows the exporter default name builder in [jmx.md](jmx.md). The first ObjectName property value becomes part of the metric name, in the order returned by the broker. The official Kafka rule file shipped with jmx_exporter applies extra renames, for example `PerSec` `Count` to a `_total` counter. Those YAML rules are a separate mapping. Reproduce a needed rename with `jmx_rules`, or scrape an existing jmx_exporter exposition.

Scrape health is `jmx_up`, `jmx_mbeans`, and `jmx_samples`.

### 3. Useful MBeans

| Signal | ObjectName | Attribute |
|--------|------------|-----------|
| Under-replicated partitions | `kafka.server:type=ReplicaManager,name=UnderReplicatedPartitions` | `Value` |
| Under min ISR | `kafka.server:type=ReplicaManager,name=UnderMinIsrPartitionCount` | `Value` |
| Active controller | `kafka.controller:type=KafkaController,name=ActiveControllerCount` | `Value` |
| Request handler idle ratio | `kafka.server:type=KafkaRequestHandlerPool,name=RequestHandlerAvgIdlePercent` | `OneMinuteRate` |
| Network processor idle ratio | `kafka.network:type=SocketServer,name=NetworkProcessorAvgIdlePercent` | `Value` |
| Messages in, all topics | `kafka.server:type=BrokerTopicMetrics,name=MessagesInPerSec` | `Count`, `OneMinuteRate` |
| Bytes in, all topics | `kafka.server:type=BrokerTopicMetrics,name=BytesInPerSec` | `Count`, `OneMinuteRate` |
| Offline log directories | `kafka.log:type=LogManager,name=OfflineLogDirectoryCount` | `Value` |
| Heap | `java.lang:type=Memory` | `HeapMemoryUsage` (`used`, `committed`, `max`) |

The same `BrokerTopicMetrics` names with a `topic` property are the per-topic rates. The Apache Kafka monitoring page lists the rest of the broker MBeans.

### 4. Limit the scrape

A broker registers MBeans for every topic and partition, plus JDK beans. An unfiltered scrape is bounded by 100000 MBeans and 100000 samples and logs a warning when a limit stops collection. Filter when the broker has many partitions, or when only broker-level series are required.

```
aggregate {
    jmx jmx://127.0.0.1:9999/jmxrmi jmx_include_object_name='java.lang:*' jmx_include_object_name='kafka.server:*' jmx_include_object_name='kafka.network:*' jmx_include_object_name='kafka.controller:*' jmx_include_object_name='kafka.coordinator.*:*' jmx_include_object_name='kafka.log:type=LogFlushStats,*' jmx_include_object_name='kafka.log:type=LogManager,*';
}
```

Quote an ObjectName pattern in a plain config. `kafka.server:*` keeps every name in that domain. `kafka.log:type=Log,*` is the per-partition log size and offset set; leave it out unless those series are required. `kafka.cluster:type=Partition,*` is also per partition.

Each JRMP wait uses the aggregate `timeout` (default 5000 ms). The timer restarts after every reply.

### 5. Password and TLS

Put the JMX user and password on the target, outside the URL:

```
aggregate {
    jmx jmx://127.0.0.1:9999/jmxrmi username=monitorRole password=secret;
}
```

On the broker, set `com.sun.management.jmxremote.authenticate=true` and point `com.sun.management.jmxremote.password.file` and `com.sun.management.jmxremote.access.file` at the HotSpot files.

For connector TLS, leave `com.sun.management.jmxremote.ssl` enabled and give Alligator the CA:

```
aggregate {
    jmx jmx://127.0.0.1:9999/jmxrmi username=monitorRole password=secret tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=broker.example;
}
```

Registry TLS uses `tls://` and `com.sun.management.jmxremote.registry.ssl=true`. The other TLS keys are in [jmx.md](jmx.md).

## Optional: jmx_exporter sidecar

Use this path when a sidecar or Java agent is already deployed, or when the exposition must match the official Kafka jmx_exporter rules exactly. Keep the librdkafka parser for offsets and lag, and keep broker JMX on loopback.

### Sidecar (standalone HTTP)

`/etc/jmx_exporter/kafka.yml` (minimal; prefer the official Kafka example from the jmx_exporter repo):

```yaml
hostPort: 127.0.0.1:9999
lowercaseOutputName: true
rules:
  - pattern: ".*"
```

```
java -jar /opt/jmx_exporter/jmx_prometheus_standalone.jar 5556 /etc/jmx_exporter/kafka.yml
```

The exporter listens on `127.0.0.1:5556` (or `0.0.0.0:5556` depending on version and flags). Check with `curl -s http://127.0.0.1:5556/metrics`.

### Same-JVM Java agent

```
export KAFKA_OPTS="$KAFKA_OPTS -javaagent:/opt/jmx_exporter/jmx_prometheus_javaagent.jar=5556:/etc/jmx_exporter/kafka.yml"
```

### Alligator scrape

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    prometheus_metrics http://127.0.0.1:5556/metrics;
}
```

`prometheus_metrics` is a passthrough: names and labels are whatever jmx_exporter emits (`jvm_*`, `kafka_server_*`, …). See [prometheus_metrics.md](prometheus_metrics.md).

Keep the exporter port on loopback and let Alligator, or a local Prometheus, pull `http://127.0.0.1:…`.
