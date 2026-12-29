**Language / Язык:** [English](../../parsers/kafka.md) | [Русский](kafka.md)

# Kafka

Парсер `kafka` ходит в **брокеры** по нативному протоколу через **librdkafka** (тот же подход, что у [kafka_exporter](https://github.com/danielqsj/kafka_exporter): metadata, offset'ы партиций, ISR/replicas, lag consumer-group).

Метрики JVM, request, network, log и replica-manager Kafka публикует по **JMX**. Их снимает нативный парсер [`jmx`](jmx.md). [Prometheus jmx_exporter](https://github.com/prometheus/jmx_exporter) остаётся, если sidecar или Java agent уже отдаёт эту exposition.

Чтобы **потреблять строки логов** (или OpenMetrics-текст) из топика и разбирать их grok / mtail / vrl / `prometheus_metrics`, укажите URL с топиком на этих handler'ах — см. [kafka_logs.md](kafka_logs.md).

| Источник | Что получаете |
|----------|----------------|
| `kafka` (этот парсер, librdkafka) | Брокеры кластера, партиции топиков, high/low offset, leader/replicas/ISR, under-replicated, members/offset/lag consumer-group |
| `jmx` | Текущие атрибуты MBean брокера и JVM: heap, GC, `BytesInPerSec`, `MessagesInPerSec`, latencies запросов, log flush, replica fetchers, состояние controller |
| `jmx_exporter` + `prometheus_metrics` | Та же поверхность JMX с именами, которые отдаёт этот exporter или его Kafka rule file |

Парсер librdkafka оставьте для offset и lag consumer-group. Для внутренностей брокера добавьте `jmx` на порт JMX.

## Configuration

```
aggregate {
    kafka kafka://127.0.0.1:9092;
}
```

Порт по умолчанию — `9092`. Дополнительные bootstrap-брокеры и опции клиента librdkafka — в query string URL (`name=value`, те же ключи, что у librdkafka):

```
aggregate {
    kafka kafka://127.0.0.1:9092?bootstrap.servers=127.0.0.1:9092,127.0.0.2:9092;
    kafka kafka://127.0.0.1:9093?security.protocol=SSL&ssl.certificate.location=/etc/kafka/certs/kafka-client.crt&ssl.key.location=/etc/kafka/certs/kafka-client.key&ssl.ca.location=/etc/kafka/certs/kafka-ca.crt&enable.ssl.certificate.verification=false;
    kafka kafka://user:secret@127.0.0.1:9092?security.protocol=SASL_SSL&sasl.mechanism=SCRAM-SHA-256&ssl.ca.location=/etc/kafka/ca.pem;
}
```

TLS (`security.protocol=SSL` / `SASL_SSL` и `ssl.*`) требует сборку, где Conan `librdkafka` собран с `ssl=True` (OpenSSL). Иначе librdkafka отклоняет эти опции с `OpenSSL not available at build time`.

Username/password в URL задают `sasl.username` / `sasl.password` и по умолчанию `SASL_PLAINTEXT` + `PLAIN`, пока query-опции их не переопределят.

Ключи только для Alligator (в librdkafka не передаются), смысл как у kafka_exporter:

| Ключ | Default | Смысл |
|------|---------|--------|
| `topic_filter` | `.*` | Regex: топики, которые включать |
| `topic_exclude` | `^$` | Regex: топики, которые пропускать |
| `group_filter` | `.*` | Regex: consumer groups, которые включать |
| `group_exclude` | `^$` | Regex: consumer groups, которые пропускать |

```
aggregate {
    kafka kafka://127.0.0.1:9092?topic_filter=^app&topic_exclude=^__&group_filter=^cg-;
}
```

Также полезно проверять процесс брокера, unit и listener'ы:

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

Имена и labels совпадают с kafka_exporter.

| Metric | Labels | Description |
|--------|--------|-------------|
| `kafka_brokers` | — | Брокеры в кластере |
| `kafka_broker_info` | `id`, `address` | Идентичность брокера (`value=1`) |
| `kafka_topic_partitions` | `topic` | Число партиций |
| `kafka_topic_partition_current_offset` | `topic`, `partition` | High watermark |
| `kafka_topic_partition_oldest_offset` | `topic`, `partition` | Low watermark |
| `kafka_topic_partition_leader` | `topic`, `partition` | ID leader-брокера |
| `kafka_topic_partition_replicas` | `topic`, `partition` | Число replicas |
| `kafka_topic_partition_in_sync_replica` | `topic`, `partition` | Число ISR |
| `kafka_topic_partition_leader_is_preferred` | `topic`, `partition` | `1`, если leader — replicas[0] |
| `kafka_topic_partition_under_replicated_partition` | `topic`, `partition` | `1`, если ISR < replicas |
| `kafka_consumergroup_members` | `consumergroup` | Члены группы |
| `kafka_consumergroup_current_offset` | `consumergroup`, `topic`, `partition` | Committed offset |
| `kafka_consumergroup_current_offset_sum` | `consumergroup`, `topic` | Сумма committed offset |
| `kafka_consumergroup_lag` | `consumergroup`, `topic`, `partition` | `high watermark − committed` (`-1`, если неизвестно) |
| `kafka_consumergroup_lag_sum` | `consumergroup`, `topic` | Сумма lag |

Серии consumer-group появляются только если группы есть и клиент может прочитать committed offsets.

## JMX брокера

Alligator читает брокер по JRMP. JVM внутри Alligator не запускается. Учётные данные, TLS, фильтры ObjectName и имена метрик — ключи target `jmx` из [jmx.md](jmx.md).

### 1. Включить JMX на брокере

Удалённый JMX выключен, пока не задан `JMX_PORT`. Kafka затем добавляет `com.sun.management.jmxremote.port` и, если этого свойства нет, `com.sun.management.jmxremote.rmi.port` с тем же значением, чтобы registry и коннектор оставались на одном порту.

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

`java.rmi.server.hostname` — адрес, который попадает в RMI stub. Укажите адрес, до которого может достучаться Alligator. JMX лучше слушать на localhost, если Alligator работает на хосте брокера.

Kafka оставляет аутентификацию и TLS для JMX выключенными, пока `KAFKA_JMX_OPTS` их не переопределит. Порт держите на loopback либо включите пароль и TLS. Безопасность удалённого JMX описана в [Monitoring](https://kafka.apache.org/documentation/#monitoring).

### 2. Сбор парсером `jmx`

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    jmx jmx://127.0.0.1:9999/jmxrmi;
}
```

Имя registry — `jmxrmi`. Тот же target принимает стандартный service URL:

```
jmx service:jmx:rmi:///jndi/rmi://127.0.0.1:9999/jmxrmi;
```

Без ключей именования каждый читаемый числовой атрибут пишется как `jmx_value`. Свойства ObjectName становятся labels:

```
jmx_value{object="kafka.server:type=ReplicaManager,name=UnderReplicatedPartitions",attribute="Value",domain="kafka.server",type="ReplicaManager",name="UnderReplicatedPartitions"} 0
```

Yammer meter вроде `MessagesInPerSec` отдаёт `Count`, `MeanRate`, `OneMinuteRate`, `FiveMinuteRate` и `FifteenMinuteRate`. Строковые атрибуты вроде `RateUnit` пропускаются. У `RequestHandlerAvgIdlePercent` доля простоя — это `OneMinuteRate` (или `MeanRate`). `Count` у этого meter — число обновлений.

Чтобы писать имена по умолчанию Prometheus JMX Exporter, задайте `jmx_exporter_names=on`. `jmx_lowercase_output_name=on` переводит эти имена в нижний регистр, как ключ YAML `lowercaseOutputName`:

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    jmx jmx://127.0.0.1:9999/jmxrmi jmx_exporter_names=on jmx_lowercase_output_name=on;
}
```

Этот режим следует сборщику имён по умолчанию из [jmx.md](jmx.md). Значение первого свойства ObjectName входит в имя метрики в том порядке, в каком его вернул брокер. Официальный Kafka rule file из jmx_exporter делает дополнительные переименования, например `Count` у `PerSec` в counter `_total`. Эти YAML-правила — отдельное отображение. Нужное переименование задаётся через `jmx_rules`, либо снимается уже развёрнутая exposition jmx_exporter.

Состояние scrape — `jmx_up`, `jmx_mbeans` и `jmx_samples`.

### 3. Полезные MBean

| Сигнал | ObjectName | Атрибут |
|--------|------------|---------|
| Under-replicated partitions | `kafka.server:type=ReplicaManager,name=UnderReplicatedPartitions` | `Value` |
| Under min ISR | `kafka.server:type=ReplicaManager,name=UnderMinIsrPartitionCount` | `Value` |
| Активный controller | `kafka.controller:type=KafkaController,name=ActiveControllerCount` | `Value` |
| Доля простоя request handler | `kafka.server:type=KafkaRequestHandlerPool,name=RequestHandlerAvgIdlePercent` | `OneMinuteRate` |
| Доля простоя network processor | `kafka.network:type=SocketServer,name=NetworkProcessorAvgIdlePercent` | `Value` |
| Сообщения in, все топики | `kafka.server:type=BrokerTopicMetrics,name=MessagesInPerSec` | `Count`, `OneMinuteRate` |
| Байты in, все топики | `kafka.server:type=BrokerTopicMetrics,name=BytesInPerSec` | `Count`, `OneMinuteRate` |
| Offline log directories | `kafka.log:type=LogManager,name=OfflineLogDirectoryCount` | `Value` |
| Heap | `java.lang:type=Memory` | `HeapMemoryUsage` (`used`, `committed`, `max`) |

Те же имена `BrokerTopicMetrics` со свойством `topic` — rates по топику. Остальные MBean брокера перечислены на странице мониторинга Apache Kafka.

### 4. Ограничить scrape

Брокер регистрирует MBean на каждый топик и партицию, плюс bean'ы JDK. Scrape без фильтра ограничен 100000 MBean и 100000 значениями и пишет предупреждение, когда лимит останавливает сбор. Фильтр нужен, если на брокере много партиций или нужны только серии уровня брокера.

```
aggregate {
    jmx jmx://127.0.0.1:9999/jmxrmi jmx_include_object_name='java.lang:*' jmx_include_object_name='kafka.server:*' jmx_include_object_name='kafka.network:*' jmx_include_object_name='kafka.controller:*' jmx_include_object_name='kafka.coordinator.*:*' jmx_include_object_name='kafka.log:type=LogFlushStats,*' jmx_include_object_name='kafka.log:type=LogManager,*';
}
```

Шаблон ObjectName в plain-конфиге берите в кавычки. `kafka.server:*` оставляет все имена этого домена. `kafka.log:type=Log,*` — размер и offset лога по партициям; этот набор можно не включать, пока такие серии не нужны. `kafka.cluster:type=Partition,*` тоже задан на партицию.

Каждое ожидание JRMP использует `timeout` aggregate (по умолчанию 5000 мс). Таймер перезапускается после каждого ответа.

### 5. Пароль и TLS

Пользователь и пароль JMX задаются на target, вне URL:

```
aggregate {
    jmx jmx://127.0.0.1:9999/jmxrmi username=monitorRole password=secret;
}
```

На брокере задайте `com.sun.management.jmxremote.authenticate=true` и укажите `com.sun.management.jmxremote.password.file` и `com.sun.management.jmxremote.access.file` на файлы HotSpot.

Для TLS коннектора оставьте `com.sun.management.jmxremote.ssl` включённым и передайте Alligator CA:

```
aggregate {
    jmx jmx://127.0.0.1:9999/jmxrmi username=monitorRole password=secret tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=broker.example;
}
```

TLS registry включается через `tls://` и `com.sun.management.jmxremote.registry.ssl=true`. Остальные ключи TLS — в [jmx.md](jmx.md).

## По желанию: sidecar jmx_exporter

Этот путь нужен, если sidecar или Java agent уже развёрнут, либо exposition должна точно совпасть с официальными Kafka-правилами jmx_exporter. Парсер librdkafka оставьте для offset и lag, а JMX брокера держите на loopback.

### Sidecar (standalone HTTP)

`/etc/jmx_exporter/kafka.yml` (минимум; лучше официальный Kafka example из репозитория jmx_exporter):

```yaml
hostPort: 127.0.0.1:9999
lowercaseOutputName: true
rules:
  - pattern: ".*"
```

```
java -jar /opt/jmx_exporter/jmx_prometheus_standalone.jar 5556 /etc/jmx_exporter/kafka.yml
```

Exporter слушает `127.0.0.1:5556` (или `0.0.0.0:5556` в зависимости от версии и флагов). Проверка: `curl -s http://127.0.0.1:5556/metrics`.

### Java agent в той же JVM

```
export KAFKA_OPTS="$KAFKA_OPTS -javaagent:/opt/jmx_exporter/jmx_prometheus_javaagent.jar=5556:/etc/jmx_exporter/kafka.yml"
```

### Сбор Alligator

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    prometheus_metrics http://127.0.0.1:5556/metrics;
}
```

`prometheus_metrics` — passthrough: имена и labels такие, как отдаёт jmx_exporter (`jvm_*`, `kafka_server_*`, …). См. [prometheus_metrics.md](prometheus_metrics.md).

Порт exporter держите на loopback, и пусть Alligator или локальный Prometheus забирает `http://127.0.0.1:…`.
